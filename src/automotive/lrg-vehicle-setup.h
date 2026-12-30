/* lrg-vehicle-setup.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVehicleSetup: what somebody has set otherwise on a vehicle, *.setup.yaml.
 *
 * docs/modules/automotive/tuning.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-motor-vehicle-def.h"

G_BEGIN_DECLS

#define LRG_TYPE_VEHICLE_SETUP (lrg_vehicle_setup_get_type ())

/**
 * LRG_VEHICLE_SETUP_ERROR:
 *
 * The domain of #LrgVehicleSetupError.
 *
 * Since: 0.50
 */
#define LRG_VEHICLE_SETUP_ERROR (lrg_vehicle_setup_error_quark ())

/**
 * LRG_VEHICLE_SETUP_FORMAT_VERSION:
 *
 * The version of *.setup.yaml that this engine reads and writes.
 *
 * Since: 0.50
 */
#define LRG_VEHICLE_SETUP_FORMAT_VERSION 1

/**
 * LrgVehicleSetupError:
 * @LRG_VEHICLE_SETUP_ERROR_FILE: a *.setup.yaml that cannot be read
 * @LRG_VEHICLE_SETUP_ERROR_KEY: the vehicle has nothing of that name to be set
 * @LRG_VEHICLE_SETUP_ERROR_VALUE: a value is out of its bounds
 * @LRG_VEHICLE_SETUP_ERROR_VEHICLE: it is for another vehicle, or its values make none
 *   together: a third gear that is shorter than the second
 *
 * Since: 0.50
 */
typedef enum
{
	LRG_VEHICLE_SETUP_ERROR_FILE,
	LRG_VEHICLE_SETUP_ERROR_KEY,
	LRG_VEHICLE_SETUP_ERROR_VALUE,
	LRG_VEHICLE_SETUP_ERROR_VEHICLE
} LrgVehicleSetupError;

LRG_AVAILABLE_IN_ALL
GQuark lrg_vehicle_setup_error_quark (void);

typedef struct _LrgVehicleSetupItem LrgVehicleSetupItem;

/**
 * LrgVehicleSetupItem:
 * @name: what files call it: `gearbox/final`, `axle:0/spring`
 * @group: what it is listed under: `Gearbox`, `Front axle`
 * @label: what people call it
 * @unit: of the four numbers, "" for none
 * @choices: (nullable) (array zero-terminated=1): what the values 0, 1, 2 are called, or
 *   %NULL for a number
 * @usual: what the file of the vehicle says
 * @least: the least that it can be set to
 * @most: the most
 * @step: how far one click of a knob goes; values between are good too
 *
 * One thing that can be set. All of it belongs to the setup.
 *
 * Since: 0.50
 */
struct _LrgVehicleSetupItem
{
	const gchar        *name;
	const gchar        *group;
	const gchar        *label;
	const gchar        *unit;
	const gchar *const *choices;
	gdouble             usual;
	gdouble             least;
	gdouble             most;
	gdouble             step;
};

/**
 * LrgVehicleSetup:
 *
 * What is set otherwise on one vehicle: a list of what there is to set, and values for some
 * of it. Without a value everything is as the file of the vehicle has it.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVehicleSetup, lrg_vehicle_setup, LRG, VEHICLE_SETUP, GObject)

/**
 * lrg_vehicle_setup_new:
 * @def: a vehicle; for one that came out of lrg_vehicle_setup_apply() it is the one that
 *   went in
 *
 * Returns: (transfer full): a setup in which nothing is set
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleSetup * lrg_vehicle_setup_new (LrgMotorVehicleDef *def);

/**
 * lrg_vehicle_setup_new_from_data:
 * @def: the vehicle it is for
 * @data: YAML
 * @length: bytes of it, or -1 when it ends with a 0
 * @source: (nullable): what errors call it
 * @error: (nullable): return location for a #GError
 *
 * Reads a setup. A key that this vehicle does not have, a value out of its bounds and
 * values that make no vehicle together are errors that name the place.
 *
 * Returns: (transfer full) (nullable): it, or %NULL with an error of
 *   %LRG_VEHICLE_SETUP_ERROR
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleSetup * lrg_vehicle_setup_new_from_data (LrgMotorVehicleDef  *def,
                                                   const gchar         *data,
                                                   gssize               length,
                                                   const gchar         *source,
                                                   GError             **error);

/**
 * lrg_vehicle_setup_new_from_file:
 * @def: the vehicle it is for
 * @path: (type filename): a *.setup.yaml
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): it, or %NULL as lrg_vehicle_setup_new_from_data(),
 *   or with a #GFileError
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleSetup * lrg_vehicle_setup_new_from_file (LrgMotorVehicleDef  *def,
                                                   const gchar         *path,
                                                   GError             **error);

/**
 * lrg_vehicle_setup_copy:
 * @self: an #LrgVehicleSetup
 *
 * Returns: (transfer full): another one with the same values
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleSetup * lrg_vehicle_setup_copy (LrgVehicleSetup *self);

/**
 * lrg_vehicle_setup_get_def:
 * @self: an #LrgVehicleSetup
 *
 * Returns: (transfer none): the vehicle as its file has it
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgMotorVehicleDef * lrg_vehicle_setup_get_def (LrgVehicleSetup *self);

/**
 * lrg_vehicle_setup_get_name:
 * @self: an #LrgVehicleSetup
 *
 * Returns: (transfer none) (nullable): what people call it
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_vehicle_setup_get_name (LrgVehicleSetup *self);

/**
 * lrg_vehicle_setup_set_name:
 * @self: an #LrgVehicleSetup
 * @name: (nullable): what people call it
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_vehicle_setup_set_name (LrgVehicleSetup *self,
                                 const gchar     *name);

/**
 * lrg_vehicle_setup_get_n_items:
 * @self: an #LrgVehicleSetup
 *
 * Returns: how many things this vehicle has that can be set
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
guint lrg_vehicle_setup_get_n_items (LrgVehicleSetup *self);

/**
 * lrg_vehicle_setup_get_item:
 * @self: an #LrgVehicleSetup
 * @i: which one; those of a group are side by side
 * @out: (out caller-allocates): what it is
 *
 * Returns: %FALSE when there are not so many
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_setup_get_item (LrgVehicleSetup     *self,
                                     guint                i,
                                     LrgVehicleSetupItem *out);

/**
 * lrg_vehicle_setup_find:
 * @self: an #LrgVehicleSetup
 * @name: as `axle:0/spring`
 *
 * Returns: which item that is, or -1
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gint lrg_vehicle_setup_find (LrgVehicleSetup *self,
                             const gchar     *name);

/**
 * lrg_vehicle_setup_get_value:
 * @self: an #LrgVehicleSetup
 * @name: an item
 *
 * Returns: what it is set to, or what is usual; 0 when there is no such item
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_vehicle_setup_get_value (LrgVehicleSetup *self,
                                     const gchar     *name);

/**
 * lrg_vehicle_setup_set_value:
 * @self: an #LrgVehicleSetup
 * @name: an item
 * @value: in its unit; of one with choices the number of a choice
 * @error: (nullable): return location for a #GError
 *
 * To set what is usual is to set nothing.
 *
 * Returns: %FALSE with %LRG_VEHICLE_SETUP_ERROR_KEY or %LRG_VEHICLE_SETUP_ERROR_VALUE;
 *   nothing is changed then
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_setup_set_value (LrgVehicleSetup  *self,
                                      const gchar      *name,
                                      gdouble           value,
                                      GError          **error);

/**
 * lrg_vehicle_setup_get_text:
 * @self: an #LrgVehicleSetup
 * @name: an item
 *
 * Returns: (transfer full) (nullable): its value as a file has it: a number, or a choice;
 *   %NULL when there is no such item
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_vehicle_setup_get_text (LrgVehicleSetup *self,
                                    const gchar     *name);

/**
 * lrg_vehicle_setup_set_text:
 * @self: an #LrgVehicleSetup
 * @name: an item
 * @text: a number, or one of its choices; also yes and no, or true and false, for on and off
 * @error: (nullable): return location for a #GError
 *
 * Returns: %FALSE as lrg_vehicle_setup_set_value()
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_setup_set_text (LrgVehicleSetup  *self,
                                     const gchar      *name,
                                     const gchar      *text,
                                     GError          **error);

/**
 * lrg_vehicle_setup_is_set:
 * @self: an #LrgVehicleSetup
 * @name: an item
 *
 * Returns: whether it is set to something else than usual
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_setup_is_set (LrgVehicleSetup *self,
                                   const gchar     *name);

/**
 * lrg_vehicle_setup_get_n_set:
 * @self: an #LrgVehicleSetup
 *
 * Returns: how many items are set
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
guint lrg_vehicle_setup_get_n_set (LrgVehicleSetup *self);

/**
 * lrg_vehicle_setup_reset:
 * @self: an #LrgVehicleSetup
 * @name: (nullable): an item, or %NULL for all of them
 *
 * Makes it as the file of the vehicle has it.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_vehicle_setup_reset (LrgVehicleSetup *self,
                              const gchar     *name);

/**
 * lrg_vehicle_setup_apply:
 * @self: an #LrgVehicleSetup
 * @error: (nullable): return location for a #GError
 *
 * The vehicle with these values. With none it is the vehicle itself, and so the same to the
 * bit.
 *
 * Returns: (transfer full) (nullable): it, or %NULL with %LRG_VEHICLE_SETUP_ERROR_VEHICLE
 *   when there is no such vehicle
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgMotorVehicleDef * lrg_vehicle_setup_apply (LrgVehicleSetup  *self,
                                              GError          **error);

/**
 * lrg_vehicle_setup_write:
 * @self: an #LrgVehicleSetup
 *
 * Returns: (transfer full): a *.setup.yaml with what is set
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_vehicle_setup_write (LrgVehicleSetup *self);

/**
 * lrg_vehicle_setup_save:
 * @self: an #LrgVehicleSetup
 * @path: (type filename): where to; what is there is replaced
 * @error: (nullable): return location for a #GError
 *
 * Returns: %FALSE with a #GFileError
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_setup_save (LrgVehicleSetup  *self,
                                 const gchar      *path,
                                 GError          **error);

G_END_DECLS
