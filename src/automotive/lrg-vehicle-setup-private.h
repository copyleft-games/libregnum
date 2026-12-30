/* lrg-vehicle-setup-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How a vehicle becomes the same vehicle with another setup, also while it drives.
 */

#pragma once

#include "lrg-combustion.h"
#include "lrg-drive-aids.h"
#include "lrg-gearbox.h"
#include "lrg-motor-vehicle.h"
#include "lrg-motor-vehicle-def.h"
#include "lrg-suspension.h"
#include "lrg-tire.h"

G_BEGIN_DECLS

/* The vehicle of a file: @self, or what it was made of by _lrg_motor_vehicle_def_tune (). */
G_GNUC_INTERNAL LrgMotorVehicleDef * _lrg_motor_vehicle_def_get_base (LrgMotorVehicleDef *self);

/* The same file with other numbers.  Its systems follow them, as if they stood in the file. */
G_GNUC_INTERNAL LrgMotorVehicleDef * _lrg_motor_vehicle_def_tune     (LrgMotorVehicleDef         *self,
                                                                     const LrgMotorVehicleSpec  *spec,
                                                                     const LrgDriveAidsSpec     *aids,
                                                                     GError                    **error);

/* What @was does and has, fuel, warm tires and turning wheels, goes into @self, which was made
 * of the same vehicle with other numbers and has no body yet.  Neither is changed when that
 * cannot be. */
G_GNUC_INTERNAL gboolean             _lrg_motor_vehicle_take_over    (LrgMotorVehicle  *self,
                                                                     LrgMotorVehicle  *was,
                                                                     GError          **error);

/* The same for its parts: what they do comes from @was, what they are stays. */
G_GNUC_INTERNAL void                 _lrg_combustion_take_over       (LrgCombustion *self,
                                                                     LrgCombustion *was);
G_GNUC_INTERNAL void                 _lrg_gearbox_take_over          (LrgGearbox    *self,
                                                                     LrgGearbox    *was);
G_GNUC_INTERNAL void                 _lrg_drive_aids_take_over       (LrgDriveAids  *self,
                                                                     LrgDriveAids  *was);
G_GNUC_INTERNAL void                 _lrg_suspension_take_over       (LrgSuspension *self,
                                                                     LrgSuspension *was);
/* @refill: its pressure is what it was made with, and not that of @was */
G_GNUC_INTERNAL void                 _lrg_tire_take_over             (LrgTire       *self,
                                                                     LrgTire       *was,
                                                                     gboolean       refill);

G_END_DECLS
