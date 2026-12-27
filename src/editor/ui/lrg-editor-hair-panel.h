/* lrg-editor-hair-panel.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hair styles of one's own: begin from one there is, change it with sliders and see it on a
 * head that turns, in wind and wet; it is written into the project, and put on the person
 * who is selected.  docs/modules/groom/make-your-own.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../ui/lrg-container.h"
#include "../../groom/lrg-hair-style.h"
#include "lrg-editor-app.h"

G_BEGIN_DECLS

#define LRG_EDITOR_HAIR_PANEL_ID "hair"

#define LRG_TYPE_EDITOR_HAIR_PANEL (lrg_editor_hair_panel_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorHairPanel, lrg_editor_hair_panel, LRG, EDITOR_HAIR_PANEL, LrgContainer)

/**
 * lrg_editor_hair_panel_new:
 * @app: the editor application
 *
 * No style is read and no hair grown before the panel is seen.
 *
 * Returns: (transfer full): the panel
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgEditorHairPanel * lrg_editor_hair_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_hair_panel_open_style:
 * @self: an #LrgEditorHairPanel
 * @name: a style of the project, or a preset
 * @error: (nullable): return location for a #GError
 *
 * What was changed in one of the project before is written first; changes to a preset that
 * was not made one's own are lost.
 *
 * Returns: %FALSE when there is none of that name
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_hair_panel_open_style (LrgEditorHairPanel  *self,
                                           const gchar         *name,
                                           GError             **error);

/**
 * lrg_editor_hair_panel_get_style:
 * @self: an #LrgEditorHairPanel
 *
 * Returns: (transfer none) (nullable): the style as it is shown
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHairStyle * lrg_editor_hair_panel_get_style (LrgEditorHairPanel *self);

/**
 * lrg_editor_hair_panel_set_value:
 * @self: an #LrgEditorHairPanel
 * @key: `ends`, `sides.length` of a place, `tie.1.height` of the first tie
 * @value: what the file would say; `none` takes a whole place or tie away
 * @error: (nullable): return location for a #GError
 *
 * As if its slider were moved.  One of the project is written a moment later, as one step
 * that can be undone.
 *
 * Returns: whether it is so now
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_hair_panel_set_value (LrgEditorHairPanel  *self,
                                          const gchar         *key,
                                          const gchar         *value,
                                          GError             **error);

/**
 * lrg_editor_hair_panel_make:
 * @self: an #LrgEditorHairPanel
 * @title: what it is to be called
 * @error: (nullable): return location for a #GError
 *
 * Writes what is shown into the project as a style of its own, which says only what is
 * different from the one it was begun from.
 *
 * Returns: whether it was written
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_hair_panel_make (LrgEditorHairPanel  *self,
                                     const gchar         *title,
                                     GError             **error);

/**
 * lrg_editor_hair_panel_use:
 * @self: an #LrgEditorHairPanel
 * @error: (nullable): return location for a #GError
 *
 * Gives the style to the person who is selected in the level.
 *
 * Returns: whether their file says so now
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_hair_panel_use (LrgEditorHairPanel  *self,
                                    GError             **error);

G_END_DECLS
