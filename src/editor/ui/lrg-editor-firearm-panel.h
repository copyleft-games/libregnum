/* lrg-editor-firearm-panel.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorFirearmPanel: what is on somebody's feet, seen from below, and what that does on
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
 * LRG_EDITOR_FIREARM_PANEL_ID:
 *
 * The dock panel id of the panel Firearms ("firearm").
 *
 * Since: 0.52
 */
#define LRG_EDITOR_FIREARM_PANEL_ID "firearm"

#define LRG_TYPE_EDITOR_FIREARM_PANEL (lrg_editor_firearm_panel_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorFirearmPanel, lrg_editor_firearm_panel, LRG, EDITOR_FIREARM_PANEL, LrgContainer)

/**
 * lrg_editor_firearm_panel_new:
 * @app: the editor application
 *
 * Returns: (transfer full): the panel
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgEditorFirearmPanel * lrg_editor_firearm_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_firearm_panel_give:
 * @self: an #LrgEditorFirearmPanel
 * @firearm: a name or a file, as #LrgFirearmComponent:firearm has it
 * @error: return location for a #GError
 *
 * What its buttons do: makes the selected node that gun, and gives it a `firearm3d` when it
 * has none.  One step to undo.
 *
 * Returns: %FALSE when nothing is selected, or there is no such firearm
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_firearm_panel_give (LrgEditorFirearmPanel  *self,
                                        const gchar            *firearm,
                                        GError                **error);

/**
 * lrg_editor_firearm_panel_fire:
 * @self: an #LrgEditorFirearmPanel
 * @shots: how many, up to 300
 *
 * Fires a series at the distance that the gun is zeroed at, one a second, on paper: the
 * level is not changed.  A click on the target does so with ten.
 *
 * Returns: %FALSE when no gun is selected that can be read
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_firearm_panel_fire (LrgEditorFirearmPanel *self,
                                        guint                  shots);

/**
 * lrg_editor_firearm_panel_get_advice:
 * @self: an #LrgEditorFirearmPanel
 *
 * Returns: what the panel says under its table: the last series, what the gun does in the
 *   level that plays, or what will not work
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_editor_firearm_panel_get_advice (LrgEditorFirearmPanel *self);

G_END_DECLS
