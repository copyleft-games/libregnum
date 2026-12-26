/* lrg-editor-materials-panel.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorMaterialsPanel: what things are made of.  A list of all materials
 * with a search, the values of the chosen one with unit, origin and a mark for
 * guesses, and "Make one like this", which writes a new file into the project.
 * Files that are changed outside are read again at once.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../ui/lrg-container.h"
#include "../../substance/lrg-substance.h"
#include "lrg-editor-app.h"

G_BEGIN_DECLS

#define LRG_EDITOR_MATERIALS_PANEL_ID "materials"

#define LRG_TYPE_EDITOR_MATERIALS_PANEL (lrg_editor_materials_panel_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorMaterialsPanel, lrg_editor_materials_panel, LRG, EDITOR_MATERIALS_PANEL, LrgContainer)

/**
 * lrg_editor_materials_panel_new:
 * @app: the editor application
 *
 * No material is read before the panel is seen.
 *
 * Returns: (transfer full): the panel
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgEditorMaterialsPanel * lrg_editor_materials_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_materials_panel_set_search:
 * @self: an #LrgEditorMaterialsPanel
 * @text: (nullable): words; each has to be in the name, title or class
 *
 * Returns: how many materials are shown then
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_materials_panel_set_search (LrgEditorMaterialsPanel *self,
                                             const gchar             *text);

/**
 * lrg_editor_materials_panel_select:
 * @self: an #LrgEditorMaterialsPanel
 * @name: (nullable): a material, %NULL for none
 *
 * Returns: %FALSE when it is not in the list
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_materials_panel_select (LrgEditorMaterialsPanel *self,
                                            const gchar             *name);

/**
 * lrg_editor_materials_panel_get_selected:
 * @self: an #LrgEditorMaterialsPanel
 *
 * Returns: (transfer none) (nullable): the chosen material
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstance * lrg_editor_materials_panel_get_selected (LrgEditorMaterialsPanel *self);

/**
 * lrg_editor_materials_panel_make_like:
 * @self: an #LrgEditorMaterialsPanel
 * @name: of the new material: "my-oak", or a title as in "Oak of the old ship"
 * @error: (nullable): return location for a #GError
 *
 * Writes `materials/NAME.material.yaml` into the open project, based on the
 * chosen material, and chooses it.  It is a step that can be undone.
 *
 * Returns: (transfer full): the path of the file, %NULL with @error set
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_editor_materials_panel_make_like (LrgEditorMaterialsPanel  *self,
                                              const gchar              *name,
                                              GError                  **error);

/**
 * lrg_editor_materials_panel_set_level_parts:
 * @self: an #LrgEditorMaterialsPanel
 * @text: (nullable): as in lrg_substance_parts_set_text()
 * @error: return location for a #GError
 *
 * Says which parts of the material system are on in the level that is open, as its
 * line "On in this level" does.  It can be undone, and is saved with the level.
 *
 * Returns: %FALSE when no level is open or @text makes no sense
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_materials_panel_set_level_parts (LrgEditorMaterialsPanel  *self,
                                                     const gchar              *text,
                                                     GError                  **error);

G_END_DECLS
