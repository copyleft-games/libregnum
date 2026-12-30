/* lrg-car-occupants-private.h - the people on the front seats of a car
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-car-system-private.h"
#include "lrg-occupant.h"

G_BEGIN_DECLS

extern G_GNUC_INTERNAL const LrgCarSystemClass _lrg_car_occupants_row;

/* Who sits there, or NULL; @object is what the row made. */
G_GNUC_INTERNAL LrgOccupant * _lrg_car_occupants_get (GObject        *object,
                                                      LrgOccupantSeat seat);

G_END_DECLS
