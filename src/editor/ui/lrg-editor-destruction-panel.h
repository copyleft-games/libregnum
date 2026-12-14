/* lrg-editor-destruction-panel.h - The editor's Destruction panel
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Shows the selected node's destructible-mesh3d settings and drives the
 * destruction sandbox (LrgEditorDestruction): make destructible, pick a
 * material, preview, the Detonate viewport tool, play, restore, the
 * exploded view, the stress overlay, anchors and baking.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../ui/lrg-container.h"
#include "../lrg-editor-math.h"
#include "lrg-editor-app.h"

G_BEGIN_DECLS

#define LRG_EDITOR_DESTRUCTION_PANEL_ID "destruction"

#define LRG_TYPE_EDITOR_DESTRUCTION_PANEL (lrg_editor_destruction_panel_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorDestructionPanel, lrg_editor_destruction_panel, LRG, EDITOR_DESTRUCTION_PANEL,
                      LrgContainer)

/**
 * lrg_editor_destruction_panel_new:
 * @app: the editor application
 *
 * Returns: (transfer full): the panel (it also registers its actions)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgEditorDestructionPanel * lrg_editor_destruction_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_destruction_panel_find:
 * @app: the editor application
 *
 * Returns: (transfer none) (nullable): the app's Destruction panel
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgEditorDestructionPanel * lrg_editor_destruction_panel_find (LrgEditorApp *app);

/**
 * lrg_editor_destruction_panel_get_detonate:
 * @self: the panel
 *
 * Returns: whether the Detonate tool owns left clicks in the viewport
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_destruction_panel_get_detonate (LrgEditorDestructionPanel *self);

/**
 * lrg_editor_destruction_panel_set_detonate:
 * @self: the panel
 * @on: whether the Detonate tool is on (it needs a preview)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_destruction_panel_set_detonate (LrgEditorDestructionPanel *self,
                                                gboolean                   on);

/**
 * lrg_editor_destruction_panel_viewport_press:
 * @self: the panel
 * @view: the viewport's view
 * @u: horizontal position in the viewport (0 .. 1)
 * @v: vertical position (0 .. 1)
 *
 * The Detonate tool: the panel's event at the chunk under the cursor.
 *
 * Returns: %TRUE when the press was the tool's
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_destruction_panel_viewport_press (LrgEditorDestructionPanel *self,
                                                      const LrgEditorView       *view,
                                                      gfloat                     u,
                                                      gfloat                     v);

G_END_DECLS
