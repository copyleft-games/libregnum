/* lrg-editor-vehicle-tune-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The page Tune of the Vehicle panel: the setup of the vehicle that is shown, group by
 * group, and what the test bench says of it.
 */

#pragma once

#include "lrg-editor-app.h"
#include "../../automotive/lrg-motor-vehicle-component.h"
#include "../../automotive/lrg-motor-vehicle-def.h"
#include "../../level/lrg-node.h"

G_BEGIN_DECLS

typedef struct _EditorVehicleTune EditorVehicleTune;

/* Fills @page, and lives as long as that. */
G_GNUC_INTERNAL EditorVehicleTune * editor_vehicle_tune_new    (LrgEditorApp             *app,
                                                                LrgWidget                *page);
/* The vehicle that is shown (NULL for none), whenever the level was looked at.  What is not
 * saved stays as long as it is the same vehicle with the same file; @again reads the file
 * in any case. */
G_GNUC_INTERNAL void                editor_vehicle_tune_look   (EditorVehicleTune        *self,
                                                                LrgNode                  *node,
                                                                LrgMotorVehicleDef       *def,
                                                                gboolean                  again);
/* Once a frame: the bench goes on.  @playing: the vehicle in the level that plays, or NULL. */
G_GNUC_INTERNAL void                editor_vehicle_tune_step   (EditorVehicleTune        *self,
                                                                LrgMotorVehicleComponent *playing);

G_END_DECLS
