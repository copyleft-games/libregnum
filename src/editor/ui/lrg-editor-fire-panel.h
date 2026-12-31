/* lrg-editor-fire-panel.h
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
 * LRG_EDITOR_FIRE_PANEL_ID:
 *
 * The dock panel id of the panel Fire ("fire").
 *
 * Since: 0.54
 */
#define LRG_EDITOR_FIRE_PANEL_ID "fire"

#define LRG_TYPE_EDITOR_FIRE_PANEL (lrg_editor_fire_panel_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorFirePanel, lrg_editor_fire_panel, LRG, EDITOR_FIRE_PANEL, LrgContainer)

/**
 * lrg_editor_fire_panel_new:
 * @app: the editor application
 *
 * Returns: (transfer full): the panel
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
LrgEditorFirePanel * lrg_editor_fire_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_fire_panel_give:
 * @self: an #LrgEditorFirePanel
 * @thing: `candle`, `torch`, `log`, `dustbin`, `armchair`, `sofa` or `car`
 * @error: return location for a #GError
 *
 * What its buttons do: makes the selected node such a fire, and gives it a `flame3d` when it has
 * none.  One step to undo.
 *
 * Returns: %FALSE when nothing is selected, or there is no such thing
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_fire_panel_give (LrgEditorFirePanel  *self,
                                     const gchar         *thing,
                                     GError             **error);

/**
 * lrg_editor_fire_panel_run:
 * @self: an #LrgEditorFirePanel
 * @seconds: how long it burns, up to 1800; 0 for what its field says
 * @error: return location for a #GError
 *
 * Works out what happens when the selected fire is lit, or what burns already when none is
 * selected.  An #LrgEditorJob does so in a copy of the level, and the panel shows what comes of it
 * once it has ended.
 *
 * Returns: %FALSE when nothing burns, or another one is worked out
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_fire_panel_run (LrgEditorFirePanel  *self,
                                    gdouble              seconds,
                                    GError             **error);

/**
 * lrg_editor_fire_panel_get_advice:
 * @self: an #LrgEditorFirePanel
 *
 * Returns: what the panel says under its table: the facts of the selected fire, how it fares in the
 *   level that plays, how far the work is, or what came of it
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_editor_fire_panel_get_advice (LrgEditorFirePanel *self);

G_END_DECLS
