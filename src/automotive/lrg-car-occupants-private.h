/* lrg-car-occupants-private.h - the people on the front seats of a car
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-car-system-private.h"
#include "lrg-motor-vehicle-component.h"
#include "lrg-occupant.h"
#include "../person/lrg-person-component.h"

G_BEGIN_DECLS

extern G_GNUC_INTERNAL const LrgCarSystemClass _lrg_car_occupants_row;

/* Who sits there, or NULL; @object is what the row made. */
G_GNUC_INTERNAL LrgOccupant * _lrg_car_occupants_get (GObject        *object,
                                                      LrgOccupantSeat seat);

/* As a seat is to be drawn, between the last two steps; FALSE: nobody is on it. */
G_GNUC_INTERNAL gboolean _lrg_motor_vehicle_component_read_seat (LrgMotorVehicleComponent *self,
                                                                 LrgOccupantSeat           seat,
                                                                 LrgOccupantReading       *out);
/* Whoever is drawn there; NULL: they left. */
G_GNUC_INTERNAL void     _lrg_motor_vehicle_component_seat      (LrgMotorVehicleComponent *self,
                                                                 LrgOccupantSeat           seat,
                                                                 LrgPersonComponent       *sitter);

G_END_DECLS
