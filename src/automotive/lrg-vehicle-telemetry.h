/* lrg-vehicle-telemetry.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVehicleTelemetry: what a vehicle did, many times a second, and as CSV.
 *
 * docs/modules/automotive/tuning.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-motor-vehicle.h"

G_BEGIN_DECLS

#define LRG_TYPE_VEHICLE_TELEMETRY  (lrg_vehicle_telemetry_get_type ())
#define LRG_VEHICLE_TELEMETRY_ERROR (lrg_vehicle_telemetry_error_quark ())

/**
 * LrgVehicleTelemetryError:
 * @LRG_VEHICLE_TELEMETRY_ERROR_FILE: a file that is no table of numbers with names
 * @LRG_VEHICLE_TELEMETRY_ERROR_SIZE: a file with more than fits into the memory it may use
 *
 * Since: 0.50
 */
typedef enum
{
	LRG_VEHICLE_TELEMETRY_ERROR_FILE,
	LRG_VEHICLE_TELEMETRY_ERROR_SIZE
} LrgVehicleTelemetryError;

/**
 * LrgVehicleTelemetry:
 *
 * A recorder for one vehicle. It only reads, so a vehicle that is recorded drives the same
 * to the bit. When its memory is full the oldest rows go.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVehicleTelemetry, lrg_vehicle_telemetry, LRG, VEHICLE_TELEMETRY, GObject)

LRG_AVAILABLE_IN_ALL
GQuark lrg_vehicle_telemetry_error_quark (void);

/**
 * lrg_vehicle_telemetry_new:
 * @rate: rows for each second, 0.1 to 1000; more than the world has steps gives one a step
 * @most_bytes: that its rows may take, or 0 for 16 MiB: about ten minutes of a car at 60 Hz
 *
 * Returns: (transfer full): an empty one
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleTelemetry * lrg_vehicle_telemetry_new (gdouble rate,
                                                 gsize   most_bytes);

/**
 * lrg_vehicle_telemetry_new_from_data:
 * @data: CSV as lrg_vehicle_telemetry_write() makes it: names with units in the first line
 * @length: bytes of it, or -1 when it ends with a 0
 * @most_bytes: that its rows may take, or 0 for 16 MiB
 * @source: (nullable): what errors call it
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): it, or %NULL with an error of
 *   %LRG_VEHICLE_TELEMETRY_ERROR that names the line
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleTelemetry * lrg_vehicle_telemetry_new_from_data (const gchar  *data,
                                                           gssize        length,
                                                           gsize         most_bytes,
                                                           const gchar  *source,
                                                           GError      **error);

/**
 * lrg_vehicle_telemetry_new_from_file:
 * @path: (type filename): a CSV file
 * @most_bytes: that its rows may take, or 0 for 16 MiB
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): it, or %NULL as lrg_vehicle_telemetry_new_from_data(),
 *   or with a #GFileError
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleTelemetry * lrg_vehicle_telemetry_new_from_file (const gchar  *path,
                                                           gsize         most_bytes,
                                                           GError      **error);

/**
 * lrg_vehicle_telemetry_record:
 * @self: an #LrgVehicleTelemetry
 * @vehicle: the vehicle
 * @seconds: how long the step was that it has just done
 *
 * To be called after each step of the world. A row is written when one is due. The first
 * vehicle says how many axles there are; one with another number begins anew.
 *
 * Returns: whether a row was written
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_telemetry_record (LrgVehicleTelemetry *self,
                                       LrgMotorVehicle     *vehicle,
                                       gdouble              seconds);

/**
 * lrg_vehicle_telemetry_clear:
 * @self: an #LrgVehicleTelemetry
 *
 * Forgets all rows, and begins at 0 s again.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_vehicle_telemetry_clear (LrgVehicleTelemetry *self);

/**
 * lrg_vehicle_telemetry_get_n_channels:
 * @self: an #LrgVehicleTelemetry
 *
 * Returns: how many channels it has, 0 before the first row
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
guint lrg_vehicle_telemetry_get_n_channels (LrgVehicleTelemetry *self);

/**
 * lrg_vehicle_telemetry_get_channel:
 * @self: an #LrgVehicleTelemetry
 * @channel: from 0; 0 is the time
 * @unit: (out) (optional) (transfer none): of its numbers, "" for none
 *
 * Returns: (transfer none) (nullable): its name, as `speed` or `axle:0/left/load`
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_vehicle_telemetry_get_channel (LrgVehicleTelemetry  *self,
                                                 guint                 channel,
                                                 const gchar         **unit);

/**
 * lrg_vehicle_telemetry_find:
 * @self: an #LrgVehicleTelemetry
 * @name: of a channel
 *
 * Returns: which one it is, or -1
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gint lrg_vehicle_telemetry_find (LrgVehicleTelemetry *self,
                                 const gchar         *name);

/**
 * lrg_vehicle_telemetry_get_n_rows:
 * @self: an #LrgVehicleTelemetry
 *
 * Returns: how many rows there are
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
guint lrg_vehicle_telemetry_get_n_rows (LrgVehicleTelemetry *self);

/**
 * lrg_vehicle_telemetry_get_n_lost:
 * @self: an #LrgVehicleTelemetry
 *
 * Returns: how many rows had to go because the memory was full
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
guint64 lrg_vehicle_telemetry_get_n_lost (LrgVehicleTelemetry *self);

/**
 * lrg_vehicle_telemetry_get_value:
 * @self: an #LrgVehicleTelemetry
 * @row: from 0, the oldest
 * @channel: from 0
 *
 * Returns: the number there; 0 where there is none
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_vehicle_telemetry_get_value (LrgVehicleTelemetry *self,
                                         guint                row,
                                         guint                channel);

/**
 * lrg_vehicle_telemetry_get_values:
 * @self: an #LrgVehicleTelemetry
 * @channel: from 0
 * @n: (out): how many there are
 *
 * Returns: (transfer full) (array length=n) (nullable): one channel from the oldest row to
 *   the newest, to be freed with g_free(); %NULL without a row or such a channel
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_vehicle_telemetry_get_values (LrgVehicleTelemetry *self,
                                           guint                channel,
                                           guint               *n);

/**
 * lrg_vehicle_telemetry_write:
 * @self: an #LrgVehicleTelemetry
 *
 * Returns: (transfer full): all of it as CSV: commas, points, a line for each row, and
 *   `name [unit]` in the first
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_vehicle_telemetry_write (LrgVehicleTelemetry *self);

/**
 * lrg_vehicle_telemetry_save:
 * @self: an #LrgVehicleTelemetry
 * @path: (type filename): where to; what is there is replaced
 * @error: (nullable): return location for a #GError
 *
 * Returns: %FALSE with a #GFileError
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_telemetry_save (LrgVehicleTelemetry  *self,
                                     const gchar          *path,
                                     GError              **error);

G_END_DECLS
