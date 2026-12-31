/* lrg-editor-foot-panel.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorFootPanel: what is on somebody's feet, seen from below, and what that does on
 * each ground.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../ui/lrg-container.h"
#include "lrg-editor-app.h"

G_BEGIN_DECLS

/**
 * LRG_EDITOR_FOOT_PANEL_ID:
 *
 * The dock panel id of the panel On Foot ("foot").
 *
 * Since: 0.51
 */
#define LRG_EDITOR_FOOT_PANEL_ID "foot"

#define LRG_TYPE_EDITOR_FOOT_PANEL (lrg_editor_foot_panel_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorFootPanel, lrg_editor_foot_panel, LRG, EDITOR_FOOT_PANEL, LrgContainer)

/**
 * lrg_editor_foot_panel_new:
 * @app: the editor application
 *
 * Returns: (transfer full): the panel
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
LrgEditorFootPanel * lrg_editor_foot_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_foot_panel_wear:
 * @self: an #LrgEditorFootPanel
 * @footwear: a kind, a name or a file, as #LrgWalkerComponent:footwear has it
 * @error: return location for a #GError
 *
 * What its buttons do: puts it on the feet of the selected node, and gives it a `walker3d`
 * when it has none.  One step to undo.
 *
 * Returns: %FALSE when nobody is selected, or there is no such footwear
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_foot_panel_wear (LrgEditorFootPanel  *self,
                                     const gchar         *footwear,
                                     GError             **error);

/**
 * lrg_editor_foot_panel_get_advice:
 * @self: an #LrgEditorFootPanel
 *
 * Returns: what the panel says under its table: what will not work, or what the feet do in
 *   the level that plays
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_editor_foot_panel_get_advice (LrgEditorFootPanel *self);

G_END_DECLS
