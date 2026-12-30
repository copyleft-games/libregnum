/* lrg-editor-vehicle-panel.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorVehiclePanel: the Vehicle panel of lrgeditor.  What the file of the selected
 * vehicle says, which systems of it are simulated, the curves of its engine, what it does
 * while the level plays, and what will not work.  It draws its axles and wheels as lines
 * in the viewports.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../debug/lrg-debug-draw.h"
#include "../../paint/lrg-paint-list.h"
#include "../../ui/lrg-container.h"
#include "../../ui/lrg-theme.h"
#include "../lrg-editor-math.h"
#include "lrg-editor-app.h"

G_BEGIN_DECLS

/**
 * LRG_EDITOR_VEHICLE_PANEL_ID:
 *
 * The dock panel id of the Vehicle panel ("vehicle").
 *
 * Since: 0.46
 */
#define LRG_EDITOR_VEHICLE_PANEL_ID "vehicle"

/**
 * LrgEditorVehiclePage:
 * @LRG_EDITOR_VEHICLE_PAGE_FILE: what the vehicle's file says
 * @LRG_EDITOR_VEHICLE_PAGE_SYSTEMS: what of it is simulated
 * @LRG_EDITOR_VEHICLE_PAGE_ENGINE: torque and power over the turns of its engine
 * @LRG_EDITOR_VEHICLE_PAGE_DRIVE: what it does while the level plays
 * @LRG_EDITOR_VEHICLE_PAGE_CHECK: what will not work
 * @LRG_EDITOR_VEHICLE_PAGE_FAULTS: what is broken while the level plays, and breaking it (since 0.48)
 * @LRG_EDITOR_VEHICLE_PAGE_CRASH: a crash test of its file, in a hall of its own (since 0.49)
 * @LRG_EDITOR_VEHICLE_PAGE_TUNE: its setup, and what a test bench says of it (since 0.50)
 *
 * The pages of the Vehicle panel.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_EDITOR_VEHICLE_PAGE_FILE,
	LRG_EDITOR_VEHICLE_PAGE_SYSTEMS,
	LRG_EDITOR_VEHICLE_PAGE_ENGINE,
	LRG_EDITOR_VEHICLE_PAGE_DRIVE,
	LRG_EDITOR_VEHICLE_PAGE_CHECK,
	LRG_EDITOR_VEHICLE_PAGE_FAULTS,
	LRG_EDITOR_VEHICLE_PAGE_CRASH,
	LRG_EDITOR_VEHICLE_PAGE_TUNE
} LrgEditorVehiclePage;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_vehicle_page_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_VEHICLE_PAGE (lrg_editor_vehicle_page_get_type ())

#define LRG_TYPE_EDITOR_VEHICLE_PANEL (lrg_editor_vehicle_panel_get_type ())
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorVehiclePanel, lrg_editor_vehicle_panel, LRG, EDITOR_VEHICLE_PANEL, LrgContainer)

/**
 * lrg_editor_vehicle_panel_new:
 * @app: the editor application
 *
 * The editor makes one itself; see lrg_editor_vehicle_panel_find().
 *
 * Returns: (transfer full): a new #LrgEditorVehiclePanel
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgEditorVehiclePanel * lrg_editor_vehicle_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_vehicle_panel_find:
 * @app: the editor application
 *
 * Returns: (transfer none) (nullable): the Vehicle panel of @app
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgEditorVehiclePanel * lrg_editor_vehicle_panel_find (LrgEditorApp *app);

/**
 * lrg_editor_vehicle_panel_get_page:
 * @self: an #LrgEditorVehiclePanel
 *
 * Returns: the page that is shown
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgEditorVehiclePage lrg_editor_vehicle_panel_get_page (LrgEditorVehiclePanel *self);

/**
 * lrg_editor_vehicle_panel_set_page:
 * @self: an #LrgEditorVehiclePanel
 * @page: the page to show
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_vehicle_panel_set_page (LrgEditorVehiclePanel *self,
                                        LrgEditorVehiclePage   page);

/**
 * lrg_editor_vehicle_panel_get_lines:
 * @self: an #LrgEditorVehiclePanel
 *
 * Returns: whether the viewports show the selected vehicle's axles, wheels and centre of
 *   mass as lines; they do at first
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_vehicle_panel_get_lines (LrgEditorVehiclePanel *self);

/**
 * lrg_editor_vehicle_panel_set_lines:
 * @self: an #LrgEditorVehiclePanel
 * @lines: whether to show them
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_vehicle_panel_set_lines (LrgEditorVehiclePanel *self,
                                         gboolean               lines);

/**
 * lrg_editor_vehicle_panel_get_n_readings:
 * @self: an #LrgEditorVehiclePanel
 *
 * Returns: how many readings of the vehicle that plays its graphs have
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_vehicle_panel_get_n_readings (LrgEditorVehiclePanel *self);

/**
 * lrg_editor_vehicle_panel_record_overlay:
 * @self: an #LrgEditorVehiclePanel
 * @draw: what records the lines
 *
 * Records the lines of the selected vehicle, by its file and not by its model.
 *
 * Returns: how many shapes there are
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_vehicle_panel_record_overlay (LrgEditorVehiclePanel *self,
                                               LrgDebugDraw          *draw);

/**
 * lrg_editor_vehicle_panel_paint:
 * @self: an #LrgEditorVehiclePanel
 * @list: the paint list of a viewport
 * @theme: its theme
 * @view: the view of the viewport
 * @ox: where the viewport begins
 * @oy: where the viewport begins
 * @scale: units of the list for each pixel of @view
 *
 * Paints the sizes beside the lines: track, wheelbase and mass.
 *
 * Returns: how many there are
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_vehicle_panel_paint (LrgEditorVehiclePanel *self,
                                      LrgPaintList          *list,
                                      LrgTheme              *theme,
                                      const LrgEditorView   *view,
                                      gfloat                 ox,
                                      gfloat                 oy,
                                      gfloat                 scale);

G_END_DECLS
