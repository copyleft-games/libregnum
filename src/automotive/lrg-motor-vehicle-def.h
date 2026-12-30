/* lrg-motor-vehicle-def.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMotorVehicleDef: a vehicle in a file, *.vehicle.yaml.
 *
 * docs/modules/automotive/file-format.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-drive-aids.h"
#include "lrg-coupling.h"
#include "lrg-motor-vehicle.h"

G_BEGIN_DECLS

/**
 * LRG_MOTOR_VEHICLE_FORMAT_VERSION:
 *
 * The version of *.vehicle.yaml that this engine reads.
 *
 * Since: 0.46
 */
#define LRG_MOTOR_VEHICLE_FORMAT_VERSION 1

#define LRG_TYPE_MOTOR_VEHICLE_DEF (lrg_motor_vehicle_def_get_type ())

/**
 * LrgMotorVehicleDef:
 *
 * What a vehicle is, read from a file: its #LrgMotorVehicleSpec, what it weighs, and the
 * aids it comes with. It does not change once it is loaded, so many vehicles can be made
 * of one.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMotorVehicleDef, lrg_motor_vehicle_def, LRG, MOTOR_VEHICLE_DEF, GObject)

/**
 * lrg_motor_vehicle_def_new_from_file:
 * @path: (type filename): a *.vehicle.yaml
 * @error: (nullable): return location for a #GError
 *
 * Reads a vehicle. A key that is not known, a number that cannot be and a vehicle that
 * would not stand are errors that name the place.
 *
 * Returns: (transfer full) (nullable): it, or %NULL with %LRG_MOTOR_VEHICLE_ERROR_FILE or
 *   a #GFileError
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgMotorVehicleDef * lrg_motor_vehicle_def_new_from_file (const gchar  *path,
                                                          GError      **error);

/**
 * lrg_motor_vehicle_def_new_from_data:
 * @data: YAML
 * @length: bytes of it, or -1 when it ends with a 0
 * @source: (nullable): what errors call it
 * @error: (nullable): return location for a #GError
 *
 * Like lrg_motor_vehicle_def_new_from_file() for text that is in memory.
 *
 * Returns: (transfer full) (nullable): it, or %NULL with %LRG_MOTOR_VEHICLE_ERROR_FILE
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgMotorVehicleDef * lrg_motor_vehicle_def_new_from_data (const gchar  *data,
                                                          gssize        length,
                                                          const gchar  *source,
                                                          GError      **error);

/**
 * lrg_motor_vehicle_def_get_name:
 * @self: an #LrgMotorVehicleDef
 *
 * Returns: (transfer none) (nullable): what people call it
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_motor_vehicle_def_get_name (LrgMotorVehicleDef *self);

/**
 * lrg_motor_vehicle_def_get_spec:
 * @self: an #LrgMotorVehicleDef
 * @spec: (out caller-allocates): where to put it
 *
 * What lrg_motor_vehicle_new() needs.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_def_get_spec (LrgMotorVehicleDef  *self,
                                     LrgMotorVehicleSpec *spec);

/**
 * lrg_motor_vehicle_def_get_aids:
 * @self: an #LrgMotorVehicleDef
 * @aids: (out caller-allocates): where to put it
 *
 * The aids it comes with: all of them, unless its file says something else.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_def_get_aids (LrgMotorVehicleDef *self,
                                     LrgDriveAidsSpec   *aids);

/**
 * lrg_motor_vehicle_def_get_mass:
 * @self: an #LrgMotorVehicleDef
 * @centre: (out caller-allocates) (array fixed-size=3) (optional): m from the origin of
 *   the body to its balance point
 * @inertia: (out caller-allocates) (array fixed-size=3) (optional): kg m2 about X, Y, Z
 *
 * What the body of it is to have, with wheels, engine and all.
 *
 * Returns: kg
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_motor_vehicle_def_get_mass (LrgMotorVehicleDef *self,
                                        gfloat             *centre,
                                        gfloat             *inertia);

/**
 * lrg_motor_vehicle_def_get_tows:
 * @self: an #LrgMotorVehicleDef
 * @place: (out caller-allocates) (array fixed-size=3) (optional): m from the origin of the
 *   body to its ball, jaw or plate
 * @kind: (out) (optional): which of these it is
 *
 * The part "tows" of its file.
 *
 * Returns: whether a trailer can hang on it
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_def_get_tows (LrgMotorVehicleDef *self,
                                         gfloat             *place,
                                         LrgCouplingKind    *kind);

/**
 * lrg_motor_vehicle_def_get_towed:
 * @self: an #LrgMotorVehicleDef
 * @place: (out caller-allocates) (array fixed-size=3) (optional): m from the origin of the
 *   body to its head, eye or pin
 * @coupling: (out caller-allocates) (optional): what it needs, for a vehicle ahead of twice
 *   its mass when it hangs on a ball, and of its own otherwise; with the brakes that its
 *   file names
 *
 * The part "towed" of its file.
 *
 * Returns: whether it is a trailer
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_def_get_towed (LrgMotorVehicleDef *self,
                                          gfloat             *place,
                                          LrgCouplingSpec    *coupling);

/**
 * LRG_MOTOR_VEHICLE_LEGS:
 *
 * How many shapes the legs of a trailer have at most.
 *
 * Since: 0.49
 */
#define LRG_MOTOR_VEHICLE_LEGS (8)

/**
 * lrg_motor_vehicle_def_get_legs:
 * @self: an #LrgMotorVehicleDef
 * @shapes: (out caller-allocates) (array fixed-size=8) (optional): which of the shapes of its
 *   body, counted from 0; only as many as it returns are written
 * @up: (out) (optional): m that they go up while it hangs on something
 *
 * The legs a trailer stands on while it is alone, "legs" in the part "towed" of its file.
 * #LrgCouplingComponent lifts them as it locks, and lets them down as it opens.
 *
 * Returns: how many shapes they are; 0 for a vehicle without
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
guint lrg_motor_vehicle_def_get_legs (LrgMotorVehicleDef *self,
                                      guint              *shapes,
                                      gfloat             *up);

/**
 * lrg_motor_vehicle_def_prepare_body:
 * @self: an #LrgMotorVehicleDef
 * @world: a world
 * @body: a body in it
 * @error: (nullable): return location for a #GError
 *
 * Gives @body the mass, the balance point and the inertia of the vehicle.
 *
 * Returns: %TRUE when it has them
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_def_prepare_body (LrgMotorVehicleDef  *self,
                                             LrgDynamicsWorld    *world,
                                             guint                body,
                                             GError             **error);

G_END_DECLS
