/* lrg-editor-weight-panel.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorWeightPanel: what does this weigh, and why?  The parts and layers of the
 * thing that is selected with their volumes, densities and warnings, what it takes to
 * push, tip and lift it, and the switches of weight for the level and the project.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../substance/lrg-substance-parts.h"
#include "../../ui/lrg-container.h"
#include "lrg-editor-app.h"

G_BEGIN_DECLS

#define LRG_EDITOR_WEIGHT_PANEL_ID "weight"

#define LRG_TYPE_EDITOR_WEIGHT_PANEL (lrg_editor_weight_panel_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorWeightPanel, lrg_editor_weight_panel, LRG, EDITOR_WEIGHT_PANEL, LrgContainer)

/**
 * lrg_editor_weight_panel_new:
 * @app: the editor application
 *
 * Nothing is weighed before the panel is seen.
 *
 * Returns: (transfer full): the panel
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgEditorWeightPanel * lrg_editor_weight_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_weight_panel_get_mass:
 * @self: an #LrgEditorWeightPanel
 *
 * Returns: what the selected thing weighs, kg; 0 when it says nothing of that
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_editor_weight_panel_get_mass (LrgEditorWeightPanel *self);

/**
 * lrg_editor_weight_panel_get_lines:
 * @self: an #LrgEditorWeightPanel
 *
 * Returns: (transfer none) (element-type LrgWeightLine): why, as in
 *   lrg_weight_explain()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
GPtrArray * lrg_editor_weight_panel_get_lines (LrgEditorWeightPanel *self);

/**
 * lrg_editor_weight_panel_get_advice:
 * @self: an #LrgEditorWeightPanel
 *
 * Returns: what the panel says under its table
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_editor_weight_panel_get_advice (LrgEditorWeightPanel *self);

/**
 * lrg_editor_weight_panel_set_switch:
 * @self: an #LrgEditorWeightPanel
 * @part: "weight", "friction", "fillings", "pushing", "sinking" or "impacts"
 * @project: %TRUE for the whole project, %FALSE for the level that is open
 * @state: on, off, or unsaid to leave it to the project or to what is usual
 * @error: return location for a #GError
 *
 * What the switches of the panel do.  In a level it can be undone; in a project it is
 * written into its project.ryaml at once.
 *
 * Returns: %FALSE when no level or no project is open, or it could not be written
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_weight_panel_set_switch (LrgEditorWeightPanel  *self,
                                             const gchar           *part,
                                             gboolean               project,
                                             LrgSubstanceSwitch     state,
                                             GError               **error);

/**
 * lrg_editor_weight_panel_get_switch:
 * @self: an #LrgEditorWeightPanel
 * @part: as in lrg_editor_weight_panel_set_switch()
 * @project: %TRUE for the project, %FALSE for the level
 *
 * Returns: what it says
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceSwitch lrg_editor_weight_panel_get_switch (LrgEditorWeightPanel *self,
                                                       const gchar          *part,
                                                       gboolean              project);

G_END_DECLS
