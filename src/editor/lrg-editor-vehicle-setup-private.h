/* lrg-editor-vehicle-setup-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Setups of the vehicles of a level: what vehicle.setup, vehicle.bench and the page Tune of
 * the Vehicle panel share.
 */

#pragma once

#include <json-glib/json-glib.h>

#include "lrg-editor-server.h"
#include "lrg-editor-vehicle-private.h"
#include "../automotive/lrg-vehicle-bench.h"
#include "../automotive/lrg-vehicle-setup.h"

G_BEGIN_DECLS

/* What the node's setup-path says, for @def: an empty setup when it says nothing. */
G_GNUC_INTERNAL LrgVehicleSetup * editor_vehicle_setup_load (LrgEditor           *editor,
                                                             const gchar         *project_dir,
                                                             LrgNode             *node,
                                                             LrgMotorVehicleDef  *def,
                                                             GError             **error);
/* Writes it to @file (nullable: to the one of its setup-path, or setups/NODE.setup.yaml of
 * the project), and has the node name that file, which is an undo step when it is new.
 * Undo does not bring back what was in the file.  Returns: (transfer full): the path as
 * the node has it */
G_GNUC_INTERNAL gchar *           editor_vehicle_setup_save (LrgEditor           *editor,
                                                             const gchar         *project_dir,
                                                             LrgNode             *node,
                                                             LrgVehicleSetup     *setup,
                                                             const gchar         *file,
                                                             GError             **error);
/* vehicle.setup without the level that plays.  @out_node, @out_setup: nullable; (transfer
 * none) and (transfer full), and @out_setup stays NULL when nothing was changed */
G_GNUC_INTERNAL JsonNode *        editor_vehicle_setup_method (LrgEditorServer   *server,
                                                               JsonObject        *params,
                                                               LrgNode          **out_node,
                                                               LrgVehicleSetup  **out_setup,
                                                               GError           **error);
G_GNUC_INTERNAL void              editor_server_register_vehicle_setup (LrgEditorServer *self);

G_END_DECLS
