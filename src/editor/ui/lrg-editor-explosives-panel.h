/* lrg-editor-explosives-panel.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorFirePanel: what burns in the level, and what happens when something is lit.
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
 * LRG_EDITOR_EXPLOSIVES_PANEL_ID:
 *
 * The dock panel id of the panel Explosives ("explosives").
 *
 * Since: 0.55
 */
#define LRG_EDITOR_EXPLOSIVES_PANEL_ID "explosives"

#define LRG_TYPE_EDITOR_EXPLOSIVES_PANEL (lrg_editor_explosives_panel_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorExplosivesPanel, lrg_editor_explosives_panel, LRG, EDITOR_EXPLOSIVES_PANEL, LrgContainer)

/**
 * lrg_editor_explosives_panel_new:
 * @app: the editor application
 *
 * Returns: (transfer full): the panel
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
LrgEditorExplosivesPanel * lrg_editor_explosives_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_explosives_panel_give:
 * @self: an #LrgEditorExplosivesPanel
 * @thing: `frag`, `smoke`, `smoke-red`, `smoke-green`, `flash`, `thermite`, `incendiary`,
 *   `charge-1kg`, `charge-10kg`, `charge-100kg` or `well`
 * @error: return location for a #GError
 *
 * What its buttons do: makes the selected node such a thing.  A grenade gets a body when the node
 * has none.  One step to undo.
 *
 * Returns: %FALSE when nothing is selected, or there is no such thing
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_explosives_panel_give (LrgEditorExplosivesPanel  *self,
                                           const gchar               *thing,
                                           GError                   **error);

/**
 * lrg_editor_explosives_panel_run:
 * @self: an #LrgEditorExplosivesPanel
 * @burns: s for which all fires of the level are lit before, up to 900; 0 for the level as it is,
 *   and below 0 for what its field says
 * @error: return location for a #GError
 *
 * Works out what happens when the selected thing is set off.  An #LrgEditorJob does so in a copy of
 * the level, and the panel shows what comes of it once it has ended.
 *
 * Returns: %FALSE when nothing that goes off is selected, or another one is worked out
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_explosives_panel_run (LrgEditorExplosivesPanel  *self,
                                          gdouble                    burns,
                                          GError                   **error);

/**
 * lrg_editor_explosives_panel_get_advice:
 * @self: an #LrgEditorExplosivesPanel
 *
 * Returns: what the panel says under its table: the facts of the selected thing, how far the work
 *   is, or what came of it
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_editor_explosives_panel_get_advice (LrgEditorExplosivesPanel *self);

G_END_DECLS
